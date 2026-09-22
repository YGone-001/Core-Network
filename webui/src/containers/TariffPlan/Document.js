import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import NProgress from 'nprogress';

import { MODEL, fetchTariffPlans, fetchTariffPlan, createTariffPlan, updateTariffPlan } from 'modules/crud/tariff-plan';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import { TariffPlan } from 'components';

const BYTES_UNITS = ['bytes', 'KB', 'MB', 'GB', 'TB'];
const BYTES_MULT  = [1, 1024, 1024*1024, 1024*1024*1024, 1024*1024*1024*1024];
const TIME_UNITS  = ['s', 'min', 'h'];
const TIME_MULT   = [1, 60, 3600];

function bestFit(n, units, mults) {
  for (let i = mults.length - 1; i >= 0; i--) {
    if (n >= mults[i] && n % mults[i] === 0) return { value: n / mults[i], unit: units[i] };
  }
  return { value: n, unit: units[0] };
}

function toRaw(value, unit, units, mults) {
  if (value == null) return 0;
  const idx = units.indexOf(unit);
  return Number(value) * (idx >= 0 ? mults[idx] : 1);
}

const defaultFormData = {
  "status": "active",
  "quota_per_grant_value": 10,
  "quota_per_grant_unit": "MB",
  "validity_time_value": 1,
  "validity_time_unit": "min",
  "volume_threshold_value": 5,
  "volume_threshold_unit": "MB",
  "rules": []
}

class Document extends Component {
  static propTypes = {
    action: PropTypes.string,
    visible: PropTypes.bool,
    onHide: PropTypes.func
  }

  state = {
    formData: defaultFormData
  }

  componentWillMount() {
    const { plan, dispatch } = this.props

    if (plan.needsFetch) {
      dispatch(plan.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { plan, status } = nextProps
    const { dispatch, action, onHide } = this.props

    if (plan.needsFetch) {
      dispatch(plan.fetch)
    }

    if (plan.data) {
      const d = plan.data;
      const q = bestFit(Number(d.quota_per_grant) || 0, BYTES_UNITS, BYTES_MULT);
      const v = bestFit(Number(d.validity_time) || 0, TIME_UNITS, TIME_MULT);
      const t = bestFit(Number(d.volume_threshold) || 0, BYTES_UNITS, BYTES_MULT);
      const rules = (d.rules || []).map(r => {
        const rq = bestFit(Number(r.quota_per_grant) || 0, BYTES_UNITS, BYTES_MULT);
        const rv = bestFit(Number(r.validity_time) || 0, TIME_UNITS, TIME_MULT);
        const rt = bestFit(Number(r.volume_threshold) || 0, BYTES_UNITS, BYTES_MULT);
        return {
          ...r,
          rating_group: r.rating_group != null ? Number(r.rating_group) : undefined,
          service_identifier: r.service_identifier != null ? Number(r.service_identifier) : undefined,
          quota_per_grant_value: rq.value, quota_per_grant_unit: rq.unit,
          validity_time_value: rv.value, validity_time_unit: rv.unit,
          volume_threshold_value: rt.value, volume_threshold_unit: rt.unit,
        };
      });
      this.setState({
        formData: {
          ...d,
          quota_per_grant_value: q.value, quota_per_grant_unit: q.unit,
          validity_time_value: v.value, validity_time_unit: v.unit,
          volume_threshold_value: t.value, volume_threshold_unit: t.unit,
          rules,
        }
      });
    } else {
      this.setState({ formData: defaultFormData });
    }

    if (status.response) {
      NProgress.configure({
        parent: 'body',
        trickleSpeed: 5
      });
      NProgress.done(true);

      const message = action === 'create' ? "New tariff plan created" : `${status.id} tariff plan updated`;

      dispatch(Notification.success({
        title: 'Tariff Plan',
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
    const { plans, action } = this.props;
    const { plan_id } = formData;

    if (action === 'create' && plans && plans.data &&
      plans.data.filter(plan => plan.plan_id === plan_id).length > 0) {
      errors.plan_id.addError(`'${plan_id}' is duplicated`);
    }

    if (formData.rules) {
      let ruleIds = formData.rules.map(r => r.rule_id);
      let duplicates = {};
      for (let i = 0; i < ruleIds.length; i++) {
        if (duplicates.hasOwnProperty(ruleIds[i])) {
          duplicates[ruleIds[i]].push(i);
        } else if (ruleIds.lastIndexOf(ruleIds[i]) !== i) {
          duplicates[ruleIds[i]] = [i];
        }
      }
      for (let key in duplicates) {
        duplicates[key].forEach(index =>
          errors.rules[index].rule_id.addError(`'${key}' is duplicated`));
      }
    }

    return errors;
  }

  handleSubmit = (formData) => {
    const { dispatch, action } = this.props;

    NProgress.configure({
      parent: '#nprogress-base-form',
      trickleSpeed: 5
    });
    NProgress.start();

    const rules = (formData.rules || []).map(r => ({
      ...r,
      quota_per_grant: toRaw(r.quota_per_grant_value, r.quota_per_grant_unit, BYTES_UNITS, BYTES_MULT),
      validity_time: toRaw(r.validity_time_value, r.validity_time_unit, TIME_UNITS, TIME_MULT),
      volume_threshold: toRaw(r.volume_threshold_value, r.volume_threshold_unit, BYTES_UNITS, BYTES_MULT),
    }));
    const submitData = {
      ...formData,
      quota_per_grant: toRaw(formData.quota_per_grant_value, formData.quota_per_grant_unit, BYTES_UNITS, BYTES_MULT),
      validity_time: toRaw(formData.validity_time_value, formData.validity_time_unit, TIME_UNITS, TIME_MULT),
      volume_threshold: toRaw(formData.volume_threshold_value, formData.volume_threshold_unit, BYTES_UNITS, BYTES_MULT),
      rules,
    };

    if (action === 'create') {
      const now = new Date().toISOString();
      dispatch(createTariffPlan({}, { ...submitData, created_at: now, updated_at: now }));
    } else if (action === 'update') {
      dispatch(updateTariffPlan(submitData.plan_id, {}, { ...submitData, updated_at: new Date().toISOString() }));
    } else {
      throw new Error(`Action type '${action}' is invalid.`);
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
      plan,
      onHide
    } = this.props

    return (
      <TariffPlan.Edit
        visible={visible}
        action={action}
        formData={this.state.formData}
        isLoading={plan.isLoading && !status.pending}
        validate={validate}
        onHide={onHide}
        onSubmit={handleSubmit}
        onError={handleError} />
    )
  }
}

Document = connect(
  (state, props) => ({
    plans: select(fetchTariffPlans(), state.crud),
    plan: select(fetchTariffPlan(props.planId), state.crud),
    status: selectActionStatus(MODEL, state.crud, props.action)
  })
)(Document);

export default Document;
