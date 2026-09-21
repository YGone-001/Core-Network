import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import { MODEL, fetchTariffPlans, deleteTariffPlan } from 'modules/crud/tariff-plan';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import {
  Layout,
  TariffPlan,
  Spinner,
  FloatingButton,
  RefreshButton,
  Blank,
  Dimmed,
  Confirm
} from 'components';

import Document from './Document';

class Collection extends Component {
  state = {
    search: '',
    refreshing: false,
    document: {
      action: '',
      visible: false,
      dimmed: false
    },
    confirm: {
      visible: false,
      planId: ''
    },
    view: {
      visible: false,
      disableOnClickOutside: false,
      planId: ''
    }
  };

  componentWillMount() {
    const { plans, dispatch } = this.props

    if (plans.needsFetch) {
      dispatch(plans.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { plans, status } = nextProps
    const { dispatch } = this.props

    if (this.state.refreshing && !nextProps.plans.isLoading) {
      this.setState({ refreshing: false });
    }

    if (plans.needsFetch) {
      dispatch(plans.fetch)
    }

    if (status.response) {
      dispatch(Notification.success({
        title: 'Tariff Plan',
        message: `${status.id} has been deleted`
      }));
      dispatch(clearActionStatus(MODEL, 'delete'));
    }

    if (status.error) {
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
        action: { label: 'Dismiss' }
      }));
      dispatch(clearActionStatus(MODEL, 'delete'));
    }
  }

  handleSearchChange = (e) => {
    this.setState({ search: e.target.value });
  }

  handleSearchClear = (e) => {
    this.setState({ search: '' });
  }

  handleRefresh = () => {
    const { dispatch } = this.props;
    this.setState({ refreshing: true });
    dispatch(fetchTariffPlans({ _refresh: Date.now() }));
  }

  documentHandler = {
    show: (action, payload) => {
      this.setState({
        document: {
          action,
          visible: true,
          dimmed: true,
          ...payload
        },
        view: {
          ...this.state.view,
          disableOnClickOutside: true
        }
      })
    },
    hide: () => {
      this.setState({
        document: {
          action: '',
          visible: false,
          dimmed: false
        },
        view: {
          ...this.state.view,
          disableOnClickOutside: false
        }
      })
    },
    actions: {
      create: () => {
        this.documentHandler.show('create');
      },
      update: (planId) => {
        this.documentHandler.show('update', { planId });
      }
    }
  }

  confirmHandler = {
    show: (planId) => {
      this.setState({
        confirm: { visible: true, planId },
        view: { ...this.state.view, disableOnClickOutside: true }
      })
    },
    hide: () => {
      this.setState({
        confirm: { ...this.state.confirm, visible: false },
        view: { ...this.state.view, disableOnClickOutside: false }
      })
    },
    actions: {
      delete: () => {
        const { dispatch } = this.props
        if (this.state.confirm.visible === true) {
          this.confirmHandler.hide();
          this.documentHandler.hide();
          this.viewHandler.hide();
          dispatch(deleteTariffPlan(this.state.confirm.planId));
        }
      }
    }
  }

  viewHandler = {
    show: (planId) => {
      this.setState({
        view: {
          planId,
          visible: true,
          disableOnClickOutside: false
        }
      });
    },
    hide: () => {
      this.setState({
        view: { ...this.state.view, visible: false }
      })
    }
  }

  render() {
    const {
      handleSearchChange,
      handleSearchClear,
      documentHandler,
      viewHandler,
      confirmHandler
    } = this;

    const { search, refreshing, document } = this.state;
    const { plans, status } = this.props
    const { isLoading, data } = plans;
    const showSpinner = isLoading || refreshing;

    return (
      <Layout.Content>
        {Object.keys(data).length > 0 && <TariffPlan.Search
          onChange={handleSearchChange}
          value={search}
          onClear={handleSearchClear} />}
        {!refreshing && <TariffPlan.List
          plans={data}
          deletedPlanId={status.id}
          onView={viewHandler.show}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          search={search}
        />}
        {showSpinner && <Spinner md />}
        <Blank
          visible={!showSpinner && !(Object.keys(data).length > 0)}
          title="ADD A TARIFF PLAN"
          body="You have no Tariff Plans... yet!"
          onTitle={documentHandler.actions.create}
        />
        <RefreshButton onClick={this.handleRefresh}/>
        <FloatingButton onClick={documentHandler.actions.create}/>
        <TariffPlan.View
          visible={this.state.view.visible}
          tariffPlan={data.filter(plan => plan.plan_id === this.state.view.planId)[0]}
          disableOnClickOutside={this.state.view.disableOnClickOutside}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          onHide={viewHandler.hide}/>
        <Document
          { ...document }
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          onHide={documentHandler.hide} />
        <Dimmed visible={document.dimmed} />
        <Confirm
          visible={this.state.confirm.visible}
          message="Delete this tariff plan?"
          onOutside={confirmHandler.hide}
          buttons={[
            { text: "CANCEL", action: confirmHandler.hide, info:true },
            { text: "DELETE", action: confirmHandler.actions.delete, danger:true }
          ]}/>
      </Layout.Content>
    )
  }
}

Collection = connect(
  (state) => ({
    plans: select(fetchTariffPlans(), state.crud),
    status: selectActionStatus(MODEL, state.crud, 'delete')
  })
)(Collection);

export default Collection;
