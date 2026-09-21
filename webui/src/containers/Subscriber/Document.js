import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import NProgress from 'nprogress';

import { MODEL, fetchSubscribers, fetchSubscriber, createSubscriber, updateSubscriber } from 'modules/crud/subscriber';
import { fetchProfiles } from 'modules/crud/profile';
import { fetchTariffSubscriber, createTariffSubscriber, updateTariffSubscriber } from 'modules/crud/tariff-subscriber';
import { fetchTariffPlans } from 'modules/crud/tariff-plan';
import { fetchTariffBalance, createTariffBalance, updateTariffBalance } from 'modules/crud/tariff-balance';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import { Subscriber } from 'components';

import traverse from 'traverse';

const formData = {
  "security": {
    k: "465B5CE8 B199B49F AA5F0A2E E238A6BC",
    amf: "8000",
    op_value: "E8ED289D EBA952E4 283B54E8 8E6183CA",
  },
  "ambr": {
    "downlink": {
      "value": 1,
      "unit": 3
    },
    "uplink": {
      "value": 1,
      "unit": 3
    }
  },
  "slice": [{
    "sst": 1,
    "default_indicator": true,
    "session": [{
        "name": "internet",
        "type": 3,
        "ambr": {
          "downlink": {
            "value": 1,
            "unit": 3
          },
          "uplink": {
            "value": 1,
            "unit": 3
          }
        },
        "qos": {
          "index": 9,
          "arp": {
            "priority_level": 8,
            "pre_emption_capability": 1,
            "pre_emption_vulnerability": 1
          }
        },
    }]
  }]
}

class Document extends Component {
  static propTypes = {
    action: PropTypes.string,
    visible: PropTypes.bool, 
    onHide: PropTypes.func
  }

  state = {
    formData
  }

  componentWillMount() {
    const { subscriber, profiles, tariffSubscriber, tariffBalance, dispatch } = this.props

    if (subscriber.needsFetch) {
      dispatch(subscriber.fetch)
    }
    if (profiles.needsFetch) {
      dispatch(profiles.fetch)
    }
    if (tariffSubscriber.needsFetch) {
      dispatch(tariffSubscriber.fetch)
    }
    if (tariffBalance.needsFetch) {
      dispatch(tariffBalance.fetch)
    }
    dispatch(fetchTariffPlans());
  }

  componentWillReceiveProps(nextProps) {
    const { subscriber, profiles, tariffSubscriber, tariffBalance, status } = nextProps
    const { dispatch, action, onHide } = this.props

    if (subscriber.needsFetch) {
      dispatch(subscriber.fetch)
    }
    if (profiles.needsFetch) {
      dispatch(profiles.fetch)
    }
    if (tariffSubscriber.needsFetch) {
      dispatch(tariffSubscriber.fetch)
    }
    if (tariffBalance.needsFetch) {
      dispatch(tariffBalance.fetch)
    }

    if (subscriber.data) {
      // Mongoose library has a problem for 64bit-long type
      //
      //   FETCH : the library returns 'Number' type for 64bit-long type
      //   CREATE/UPDATE : the library returns 'String' type for 64bit-long type
      //
      // In this case, I cannot avoid json-schema validation function
      // So, I've changed the type from 'String' to 'Number' if the key name is 'downlink' and 'uplink'
      // 
      //    The followings are changed from 'String' to 'Number' after DB CREATE or UPDATE
      //     - ambr.downlink, ambr.uplink, qos.mbr.downlink, qos.mbr.uplink, qos.gbr.downlink, qos.gbr.uplink
      // 
      //traverse(subscriber.data).forEach(function(x) {
      //  if (this.key == 'downlink') this.update(Number(x));
      //  if (this.key == 'uplink') this.update(Number(x));
      //})

      if (subscriber.data.security) {
        if (subscriber.data.security.opc) {
          subscriber.data.security.op_type = 0;
          subscriber.data.security.op_value = subscriber.data.security.opc;
        } else {
          subscriber.data.security.op_type = 1;
          subscriber.data.security.op_value = subscriber.data.security.op;
        }
      }

      // Merge OCS subscriber and balance data into formData
      const mergedData = { ...subscriber.data };
      const ocs = {
        plan_id: '',
        status: 'active',
        data_total: { value: 0, unit: 3 },
        voice_total: { value: 0, unit: 1 },
        sms_total: 0,
      };
      if (tariffSubscriber && tariffSubscriber.data) {
        ocs.plan_id = tariffSubscriber.data.plan_id || '';
        ocs.status = tariffSubscriber.data.status || 'active';
        this.setState({ hasTariffSubscriber: true });
      } else {
        this.setState({ hasTariffSubscriber: false });
      }
      if (tariffBalance && tariffBalance.data) {
        // Convert bytes to best-fit value+unit
        const bytes = tariffBalance.data.data_total || 0;
        const dataUnits = [1, 1024, 1024*1024, 1024*1024*1024, 1024*1024*1024*1024];
        let bestDataUnit = 0;
        for (let i = dataUnits.length - 1; i >= 0; i--) {
          if (bytes >= dataUnits[i] && bytes % dataUnits[i] === 0) {
            bestDataUnit = i;
            break;
          }
        }
        ocs.data_total = { value: bytes / dataUnits[bestDataUnit], unit: bestDataUnit };

        // Convert seconds to smallest matching unit (prefer min/s over h)
        const seconds = tariffBalance.data.voice_total || 0;
        const voiceUnits = { 0: 1, 1: 60, 2: 3600 };
        let bestVoiceUnit = 0;
        // Try from smallest unit first, stop at first match
        for (const [key, mult] of Object.entries(voiceUnits)) {
          if (seconds >= mult && seconds % mult === 0) {
            bestVoiceUnit = Number(key);
            break;
          }
        }
        ocs.voice_total = { value: seconds / voiceUnits[bestVoiceUnit], unit: bestVoiceUnit };

        ocs.sms_total = Number(tariffBalance.data.sms_total) || 0;
        this.setState({ hasTariffBalance: true });
      } else {
        this.setState({ hasTariffBalance: false });
      }
      // Shift enum values +1 (react-jsonschema-form treats 0 as empty)
      mergedData.subscriber_status = (mergedData.subscriber_status != null ? mergedData.subscriber_status : 0) + 1;
      mergedData.operator_determined_barring = (mergedData.operator_determined_barring != null ? mergedData.operator_determined_barring : 0) + 1;

      mergedData.ocs = ocs;
      this.setState({ formData: mergedData })
    } else {
      this.setState({ formData });
    }

    if (status.response) {
      NProgress.configure({ 
        parent: 'body',
        trickleSpeed: 5
      });
      NProgress.done(true);

      const message = action === 'create' ? "New subscriber created" : `${status.id} subscriber updated`;

      dispatch(Notification.success({
        title: 'Subscriber',
        message
      }));

      dispatch(clearActionStatus(MODEL, action));
      onHide();
    } 

    if (status.error) {
      NProgress.configure({ 
        parent: 'body',
        trickleSpeed: 5
      });
      NProgress.done(true);

      const response = ((status || {}).error || {}).response || {};

      let title = 'Unknown Code';
      let message = 'Unknown Error';
      if (response.data && response.data.name && response.data.message) {
        title = response.data.name;
        message = response.data.message;
      } else {
        title = response.status;
        message = response.statusText;
      }

      dispatch(Notification.error({
        title,
        message,
        autoDismiss: 0,
        action: {
          label: 'Dismiss',
          callback: () => onHide()
        }
      }));
      dispatch(clearActionStatus(MODEL, action));
    }
  }

  validate = (formData, errors) => {
    const { subscribers, action, status } = this.props;
    const { imsi } = formData;

    if (action === 'create' && subscribers && subscribers.data &&
      subscribers.data.filter(subscriber => subscriber.imsi === imsi).length > 0) {
      errors.imsi.addError(`'${imsi}' is duplicated`);
    }

//    In Editing-mode, this is not working!
//    More study is needed.
//
//    if (formData.msisdn) {
//      formData.msisdn.map(msisdn => {
//        if (subscribers.data.filter(subscriber => subscriber.msisdn.includes(msisdn)).length > 0) {
//          errors.msisdn.addError(`'${msisdn}' is duplicated`);
//        }
//      });

    if (formData.msisdn) {
      const { msisdn } = formData;
      if (msisdn && msisdn.length > 1 && msisdn[0] === msisdn[1])
        errors.msisdn.addError(`'${msisdn[1]}' is duplicated`);
    }

    if (formData.slice) {
      let s_nssais = formData.slice.map(slice => {
        return JSON.stringify({ sst: slice.sst, sd: slice.sd })
      });
      let duplicates = {};
      for (let i = 0; i < s_nssais.length; i++) {
        if (duplicates.hasOwnProperty(s_nssais[i])) {
          duplicates[s_nssais[i]].push(i);
        } else if (s_nssais.lastIndexOf(s_nssais[i]) !== i) {
          duplicates[s_nssais[i]] = [i];
        }
      }
      for (let key in duplicates) {
        duplicates[key].forEach(index =>
          errors.slice[index].sst.addError(`${key} is duplicated`));
      }
    }

    for (let i = 0; i < formData.slice.length; i++) {
      let names = formData.slice[i].session.map(session => {
        return session.name
      });
      let duplicates = {};
      for (let j = 0; j < names.length; j++) {
        if (duplicates.hasOwnProperty(names[j])) {
          duplicates[names[j]].push(j);
        } else if (names.lastIndexOf(names[j]) !== j) {
          duplicates[names[j]] = [j];
        }
      }
      for (let key in duplicates) {
        duplicates[key].forEach(index => 
          errors.slice[i].session[index].name.addError(`'${key}' is duplicated`));
      }
    }

    if (!formData.slice.some(slice => slice.default_indicator == true)) {
      for (let i = 0; i < formData.slice.length; i++) {
        errors.slice[i].default_indicator.addError(
            `At least 1 Default S-NSSAI is required`);
      }
    }

    return errors;
  }

  handleSubmit = (formData) => {
    const { dispatch, action } = this.props;
    const { hasTariffSubscriber, hasTariffBalance } = this.state;

    // Extract OCS fields before sending subscriber data
    const { ocs, ...subscriberData } = formData;

    // Shift enum values back -1 (form uses 1-based to avoid 0-as-empty issue)
    subscriberData.subscriber_status = (subscriberData.subscriber_status || 1) - 1;
    subscriberData.operator_determined_barring = (subscriberData.operator_determined_barring || 1) - 1;

    if (subscriberData.security) {
      if (subscriberData.security.op_type === 1) {
        subscriberData.security.op = subscriberData.security.op_value;
        subscriberData.security.opc = null;
      } else {
        subscriberData.security.op = null;
        subscriberData.security.opc = subscriberData.security.op_value;
      }
    }

    NProgress.configure({
      parent: '#nprogress-base-form',
      trickleSpeed: 5
    });
    NProgress.start();

    // Dispatch subscriber CRUD
    if (action === 'create') {
      const now = new Date().toISOString();
      dispatch(createSubscriber({}, { ...subscriberData, created_at: now, updated_at: now }));
    } else if (action === 'update') {
      dispatch(updateSubscriber(subscriberData.imsi, {}, { ...subscriberData, updated_at: new Date().toISOString() }));
    } else {
      throw new Error(`Action type '${action}' is invalid.`);
    }

    // Dispatch OCS subscriber CRUD
    const msisdnList = subscriberData.msisdn || [];
    const ocsData = {
      imsi: subscriberData.imsi,
      msisdn: msisdnList.length > 0 ? msisdnList[0] : '',
      plan_id: (ocs && ocs.plan_id) || '',
      status: (ocs && ocs.status) || 'active',
    };
    if (action === 'update' && hasTariffSubscriber) {
      dispatch(updateTariffSubscriber(subscriberData.imsi, {}, { ...ocsData, updated_at: new Date().toISOString() }));
    } else {
      const now = new Date().toISOString();
      dispatch(createTariffSubscriber({}, { ...ocsData, created_at: now, updated_at: now }));
    }

    // Dispatch OCS balance CRUD
    const dataTotal = (ocs && ocs.data_total) || { value: 0, unit: 3 };
    const dataUnits = [1, 1024, 1024*1024, 1024*1024*1024, 1024*1024*1024*1024];
    const voiceTotal = (ocs && ocs.voice_total) || { value: 0, unit: 1 };
    const voiceUnits = { 0: 1, 1: 60, 2: 3600 };
    const newDataTotal = Math.round((dataTotal.value || 0) * dataUnits[dataTotal.unit || 0]);
    const newVoiceTotal = Math.round((voiceTotal.value || 0) * (voiceUnits[voiceTotal.unit] || 60));
    const newSmsTotal = (ocs && ocs.sms_total) || 0;

    // Get current balance to calculate available
    const { tariffBalance } = this.props;
    const cur = (tariffBalance && tariffBalance.data) || {};
    const dataUsed = Number(cur.data_used) || 0;
    const dataReserved = Number(cur.data_reserved) || 0;
    const voiceUsed = Number(cur.voice_used) || 0;
    const voiceReserved = Number(cur.voice_reserved) || 0;
    const smsUsed = Number(cur.sms_used) || 0;

    const balanceData = {
      imsi: subscriberData.imsi,
      data_total: newDataTotal,
      data_used: dataUsed,
      data_reserved: dataReserved,
      data_available: Math.max(0, newDataTotal - dataUsed - dataReserved),
      voice_total: newVoiceTotal,
      voice_used: voiceUsed,
      voice_reserved: voiceReserved,
      voice_available: Math.max(0, newVoiceTotal - voiceUsed - voiceReserved),
      sms_total: newSmsTotal,
      sms_used: smsUsed,
      sms_available: Math.max(0, newSmsTotal - smsUsed),
      version: 1,
    };
    if (action === 'update' && hasTariffBalance) {
      dispatch(updateTariffBalance(subscriberData.imsi, {}, { ...balanceData, updated_at: new Date().toISOString() }));
    } else {
      const now = new Date().toISOString();
      dispatch(createTariffBalance({}, { ...balanceData, created_at: now, updated_at: now }));
    }
  }

  handleError = errors => {
    const { dispatch } = this.props;
    errors.map(error =>
      dispatch(Notification.error({
        title: 'Validation Error',
        message: error.stack
      }))
    )
  }

  render() {
    const {
      validate,
      handleSubmit,
      handleError
    } = this;

    const {
      visible,
      action,
      status,
      subscriber,
      profiles,
      tariffPlans,
      onHide
    } = this.props

    return (
      <Subscriber.Edit
        visible={visible}
        action={action}
        formData={this.state.formData}
        profiles={profiles.data}
        plans={tariffPlans.data}
        isLoading={subscriber.isLoading && !status.pending}
        validate={validate}
        onHide={onHide}
        onSubmit={handleSubmit}
        onError={handleError} />
    )
  }
}

Document = connect(
  (state, props) => ({
    subscribers: select(fetchSubscribers(), state.crud),
    subscriber: select(fetchSubscriber(props.imsi), state.crud),
    profiles: select(fetchProfiles(), state.crud),
    tariffSubscriber: select(fetchTariffSubscriber(props.imsi), state.crud),
    tariffBalance: select(fetchTariffBalance(props.imsi), state.crud),
    tariffPlans: select(fetchTariffPlans(), state.crud),
    status: selectActionStatus(MODEL, state.crud, props.action)
  })
)(Document);

export default Document;
