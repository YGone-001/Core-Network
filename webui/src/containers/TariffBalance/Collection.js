import { Component } from 'react';
import PropTypes from 'prop-types';
import { connect } from 'react-redux';

import { MODEL, fetchTariffBalances, deleteTariffBalance } from 'modules/crud/tariff-balance';
import { fetchTariffSubscribers } from 'modules/crud/tariff-subscriber';
import { clearActionStatus } from 'modules/crud/actions';
import { select, selectActionStatus } from 'modules/crud/selectors';
import * as Notification from 'modules/notification/actions';

import {
  Layout,
  TariffBalance,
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
      imsi: ''
    },
    view: {
      visible: false,
      disableOnClickOutside: false,
      imsi: ''
    }
  };

  componentWillMount() {
    const { balances, tariffSubscribers, dispatch } = this.props

    // Clear stale create status from background create (e.g. from Subscriber edit)
    dispatch(clearActionStatus(MODEL, 'create'));

    if (balances.needsFetch) {
      dispatch(balances.fetch)
    }
    if (tariffSubscribers.needsFetch) {
      dispatch(tariffSubscribers.fetch)
    }
  }

  componentWillReceiveProps(nextProps) {
    const { balances, tariffSubscribers, status } = nextProps
    const { dispatch } = this.props

    if (this.state.refreshing && !nextProps.balances.isLoading) {
      this.setState({ refreshing: false });
    }

    if (balances.needsFetch) {
      dispatch(balances.fetch)
    }
    if (tariffSubscribers.needsFetch) {
      dispatch(tariffSubscribers.fetch)
    }

    if (status.response) {
      dispatch(Notification.success({
        title: 'Tariff Balance',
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
    dispatch(fetchTariffBalances({ _refresh: Date.now() }));
  }

  documentHandler = {
    show: (action, payload) => {
      this.setState({
        document: { action, visible: true, dimmed: true, ...payload },
        view: { ...this.state.view, disableOnClickOutside: true }
      })
    },
    hide: () => {
      this.setState({
        document: { action: '', visible: false, dimmed: false },
        view: { ...this.state.view, disableOnClickOutside: false }
      })
    },
    actions: {
      create: () => {
        this.documentHandler.show('create');
      },
      update: (imsi) => {
        this.documentHandler.show('update', { imsi });
      }
    }
  }

  confirmHandler = {
    show: (imsi) => {
      this.setState({
        confirm: { visible: true, imsi },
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
          dispatch(deleteTariffBalance(this.state.confirm.imsi));
        }
      }
    }
  }

  viewHandler = {
    show: (imsi) => {
      this.setState({
        view: { imsi, visible: true, disableOnClickOutside: false }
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
    const { balances, tariffSubscribers, status } = this.props
    const { isLoading, data } = balances;
    const showSpinner = isLoading || refreshing;

    return (
      <Layout.Content>
        {Object.keys(data).length > 0 && <TariffBalance.Search
          onChange={handleSearchChange}
          value={search}
          onClear={handleSearchClear} />}
        {!refreshing && <TariffBalance.List
          balances={data}
          deletedImsi={status.id}
          onView={viewHandler.show}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          search={search}
        />}
        {showSpinner && <Spinner md />}
        <Blank
          visible={!showSpinner && !(Object.keys(data).length > 0)}
          title="ADD A BALANCE"
          body="You have no Tariff balances... yet!"
          onTitle={documentHandler.actions.create}
        />
        <RefreshButton onClick={this.handleRefresh}/>
        <FloatingButton onClick={documentHandler.actions.create}/>
        <TariffBalance.View
          visible={this.state.view.visible}
          balance={data.filter(b => b.imsi === this.state.view.imsi)[0]}
          disableOnClickOutside={this.state.view.disableOnClickOutside}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          onHide={viewHandler.hide}/>
        <Document
          { ...document }
          tariffSubscribers={tariffSubscribers}
          onEdit={documentHandler.actions.update}
          onDelete={confirmHandler.show}
          onHide={documentHandler.hide} />
        <Dimmed visible={document.dimmed} />
        <Confirm
          visible={this.state.confirm.visible}
          message="Delete this balance?"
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
    balances: select(fetchTariffBalances(), state.crud),
    tariffSubscribers: select(fetchTariffSubscribers(), state.crud),
    status: selectActionStatus(MODEL, state.crud, 'delete')
  })
)(Collection);

export default Collection;
